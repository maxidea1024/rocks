#pragma once

#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

// 본문을 가진 에셋(레벨·prefab)의 쿠킹에 Sparks 클래스가 넣는 입력이다(Docs/Design/LevelPackage/
// 03-SaveLoad.ko.md 3.7절, Docs/Design/ScriptRuntime/54-EI11.ko.md 54.4절). 에셋 쿠커 모듈은
// 스크립트 runtime에 의존하지 않으므로 Sparks 쪽(ScriptClassKeys)이 구현해 쿠킹 처리기에 건다.
namespace rocks {

// 본문 형마다 cookKey에 넣을 것과, 함께 상주시킬 에셋을 답한다. 프로그램이 바뀌면 그 클래스를 쓰는
// 에셋만 다시 쿠킹하게 하고, 클래스가 함수에서 쓰는 하드 에셋을 그 에셋과 함께 올린다
// (Docs/Design/SparksRelease.ko.md 4.1절).
//
// 사용 예(쿠킹 commandlet):
//   ScriptClassKeys keys(allocator);
//   if (auto built = keys.Build(program, &lookup); !built) { return built; }
//   levelProcessor.SetScriptClassCookSource(&keys);
//   prefabProcessor.SetScriptClassCookSource(&keys);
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

} // namespace rocks
