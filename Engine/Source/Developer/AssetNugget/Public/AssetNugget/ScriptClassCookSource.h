#pragma once

#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

// Sparks 클래스를 고르거나 담는 에셋의 쿠킹에 그 클래스가 넣는 입력이다(Docs/Design/SparksRelease.
// ko.md 4.1절, Docs/Design/ScriptRuntime/54-EI11.ko.md 54.4·54.8절). 에셋 쿠커 모듈은 스크립트
// runtime에 의존하지 않으므로 Sparks 쪽(ScriptClassKeys)이 구현하고, 쿠킹 처리기 표와 레벨·prefab
// 처리기에 건다.
namespace rocks {

// 클래스마다 cookKey에 넣을 것과, 함께 상주시킬 에셋을 답한다. 프로그램이 바뀌면 그 클래스를 쓰는
// 에셋만 다시 쿠킹하게 하고, 클래스가 함수에서 쓰는 하드 에셋을 그 에셋과 함께 올린다.
//
// 사용 예(쿠킹 commandlet):
//   ScriptClassKeys keys(allocator);
//   if (auto built = keys.Build(program, &lookup); !built) { return built; }
//   SetProductScriptClassCookSource(processors, &keys);
//
// 구현은 처리기보다 오래 산다. 두 함수는 쿠킹 실행기 스레드와 에디터 원천의 준비 스레드가 동시에
// 부를 수 있다.
class ScriptClassCookSource {
public:
    virtual ~ScriptClassCookSource() = default;

    // type이 Sparks 클래스면 그 클래스를 정의한 모듈과 import 닫힘의 (경로, contentHash)를 경로
    // 순으로, 모듈마다 에셋 리터럴이 가리키는 AssetId와 함께 writer에 쓰고 true, 아니면 false다.
    // writer는 형마다 새것이고 거짓이면 쓴 byte는 버린다. 오류는 키 유도 실패다.
    virtual Result<bool> WriteClassKey(NuggetKeyWriter& writer, TypeId type) const noexcept = 0;

    // type이 Sparks 클래스면 그 클래스가 함수에서 쓰는 하드 에셋(본문의 `Asset("...")`)을 out 끝에
    // 더한다(순서·중복은 정하지 않는다). 아니면 아무것도 더하지 않는다. 오류: 할당 실패.
    virtual Result<void> AppendClassAssets(TypeId type, Array<AssetId>& out) const noexcept = 0;
};

// 바꿀 수 있는 공급 하나로 넘기는 이음이다. 비어 있으면 모든 클래스가 Sparks 클래스가 아니라고
// 답한다. 처리기 표에는 이음을 한 번 걸어 두고, 프로그램을 여닫을 때 이음의 공급만 바꾼다(표가
// 이음보다 먼저 없어져도 된다).
//
// 사용 예:
//   table.SetScriptClassCookSource(&link);   // 등록할 때 한 번
//   link.Set(scripts.KeySource());           // 쿠킹 앞
//   link.Set(nullptr);                       // 공급이 없어지기 전
//
// Set은 쿠킹이 도는 동안 부르지 않는다. 공급은 다음 Set까지 산다.
class ROCKS_ASSETNUGGET_API ScriptClassCookSourceLink final : public ScriptClassCookSource {
public:
    void Set(const ScriptClassCookSource* source) noexcept {
        source_ = source;
    }

    Result<bool> WriteClassKey(NuggetKeyWriter& writer, TypeId type) const noexcept override;
    Result<void> AppendClassAssets(TypeId type, Array<AssetId>& out) const noexcept override;

private:
    const ScriptClassCookSource* source_ = nullptr;
};

// types(중복 없음) 가운데 Sparks 클래스마다 (타입, 그 클래스를 정의한 코드의 digest)를 목록으로
// writer에 쓴다. 클래스가 없거나 source가 null이면 빈 목록을 쓴다(길이를 늘 쓰므로 뒤에 다른
// 입력이 와도 된다). 클래스 코드가 바뀌면 그 클래스를 쓰는 에셋만 다시 쿠킹한다.
//
// 사용 예(처리기의 WriteDerivedKey):
//   return WriteScriptClassKeys(writer, scriptClasses_, bodyTypes.View(), *allocator_);
//
// 오류: source의 오류, 할당 실패.
ROCKS_ASSETNUGGET_API Result<void> WriteScriptClassKeys(NuggetKeyWriter& writer,
                                                        const ScriptClassCookSource* source,
                                                        Span<const TypeId> types,
                                                        Allocator& allocator) noexcept;

} // namespace rocks
