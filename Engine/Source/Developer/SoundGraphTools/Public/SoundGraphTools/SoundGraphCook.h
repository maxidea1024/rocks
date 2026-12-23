#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>

// SoundGraph 쿠킹 처리기다(Docs/Design/AudioSystem 3.57.18절 — AU10f4a). 에디터 문서를 에셋 clips
// 표로 다시 컴파일해 program bulk를 쿠킹 패키지에 싣는다(쿠킹 값은 지역에 만든 뒤 교환·쓰기·교환).
// 컴파일이 참조 배열에 없는 에셋 때문에 실패하면 실패 진단 SoundGraphReferencesOutOfSync(related =
// 빠진 에셋, detail = 진단 코드), 그 밖의 컴파일 실패는 실패 진단 SoundGraphCompileFailed(detail =
// 첫 Error 진단 코드), oneShot인데 OnFinished가 이어지지 않으면 경고 SoundGraphNoFinish다. 컴파일은
// 빠르고 결정적이라 너겟을 쓰지 않는다 — 노드 종류 버전·컴파일 규칙이 바뀌면 처리기 버전 Guid를
// 바꾼다. 문서가 부르는 Patch는 의존 열기(CookContext.dependencies)로 모은다(3.57.46절 — Patch는
// Build 의존이다).
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   SoundGraphCookProcessor graphCook(allocator);
//   context.cookProcessors = {&RegisterSoundGraphCookProcessor, &graphCook};
namespace rocks {

// 처리기 정체성이다(버전 1: AU10f4a 첫 판, 2: AU10f9a Patch 펼치기, 3: AU10f9b1 공유 묶음·프로그램
// 형식 판 8 — 3.57.46절, 4: AU10f10d1 프로그램 형식 판 9 — 3.57.47절). 컴파일 규칙이나 프로그램
// 형식 판이 바뀌면 올린다(옛 쿠킹 결과를 다시 만든다).
inline constexpr NuggetProcessorId SoundGraphCookProcessorId{
    Guid{0x524f434b534e4447ull, 0x0000000000000001ull},
    Guid{0x524f434b534e4756ull, 0x0000000000000004ull}};

class ROCKS_SOUNDGRAPHTOOLS_API SoundGraphCookProcessor final : public CookProcessor {
public:
    // allocator는 노드 등록표(처음 Cook 때 그 Registry NamePool로 만든다)가 쓴다. 처리기보다 오래
    // 산다.
    explicit SoundGraphCookProcessor(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return SoundGraphCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override;

private:
    Result<const soundgraph::SoundGraphNodeRegistry*> NodesFor(NamePool& names) const noexcept;

    Allocator* allocator_;
    mutable UniquePtr<soundgraph::SoundGraphNodeRegistry> nodes_;
    mutable NamePool* nodesNames_ = nullptr;
};

// 쿠킹 처리기 등록이다(state = SoundGraphCookProcessor*, 명령 동안 산다). 오류: null state
// InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
RegisterSoundGraphCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
