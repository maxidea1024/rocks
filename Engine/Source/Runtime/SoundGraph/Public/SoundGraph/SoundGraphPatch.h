#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <NodeGraph/GraphDocument.h>

// SoundGraph Patch 에셋이다(Docs/Design/AudioSystem 3.57.46절, UE UMetaSoundPatch 대응). 혼자
// 재생하지 않는 하위 그래프다 — SoundGraph·다른 Patch 문서의 `Sound.Patch` 노드가 부르고, 컴파일이
// 그 자리에 Patch 문서를 펼친다(프로그램에 Patch가 남지 않는다). 그래서 필드는 EditorOnly 문서·
// 배치뿐이고 쿠킹 패키지는 빈 객체다. 부르는 그래프는 Patch를 Build 의존으로 둔다
// (RegisterSoundGraphAssetHooks).
//
// 문서 interface: 입력 = 입력 형식 노드(`Sound.InputFormat.*`)의 `In i`와 `Sound.Input.*`(이름 순),
// 출력 = 출력 노드(`Sound.Output.*` — 선택)의 `Out i`와 `Sound.ValueOutput.*`(이름 순)이다.
//
// 사용 예(편집 도구 — 새 Patch):
//   auto created = registry.NewObject<SoundGraphPatch>(access, TypeIdOf<SoundGraphPatch>(),
//                                                      package, "");
//   // created의 document에 노드를 더하고 CheckSoundGraphPatch로 검사한다(SoundGraphTools).
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
namespace rocks {

ROCKS_CLASS()
class ROCKS_SOUNDGRAPH_API SoundGraphPatch final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundGraphPatch(Allocator& allocator) noexcept
#if ROCKS_WITH_EDITOR_DATA
        : document(allocator), layout(allocator)
#endif
    {
        (void)allocator;
    }

#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocument document;
    ROCKS_PROPERTY(EditorOnly) nodegraph::GraphDocumentLayout layout;
#endif
};

} // namespace rocks
