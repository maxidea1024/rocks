#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "VirtualTextureStatus.h"
#include "VirtualTextureStatusIssue.h"
#include "VirtualTextureStatusQueries.h"
#include "VolumePainterSearches.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;

} // namespace rocks

namespace rocks::editor {

class EditorWorldServices;
class InspectorClassLayouts;
class InspectorLayoutBuilder;
class VirtualTextureStatusRow;

// 가상 텍스처 볼륨, 물체, 지형의 "Virtual Texture" 묶음에 상태 행을 더하는 Inspector 배치다
// (Docs/Design/VirtualTexture 9.1.3절). 고른 것 모두의 문제를 한 행에 적고, 문제가 없으면 행을
// 숨긴다. 편집 World 밖의 객체(prefab 원형 등)에는 행이 없다.
//
// 속성 창은 레벨을 고칠 때만 행을 다시 묻는다. 머티리얼의 컴파일이나 에셋의 저장처럼 편집이 아닌
// 변화는 프레임마다 부르는 Tick이 따라간다.
//
// 사용 예(모듈의 Startup과 Shutdown):
//   auto details = SharedPtr<VirtualTextureStatusDetails>::TryMake(allocator, services,
//                                                                  Move(queries));
//   (void)details.Value()->Register(inspector->ClassLayouts());
//   ... Tick과 NeedsFrames를 ShellFrameExtension으로 등록한다 ...
//   details.Value()->Unregister();
//
// 수명: services와 등록부는 Unregister까지 산다. 행은 이 객체를 약하게 잡으므로 보기가 더 오래
// 살아도 된다. UI 스레드 전용이다.
class VirtualTextureStatusDetails final : public EnableSharedFromThis<VirtualTextureStatusDetails> {
public:
    // 이만큼의 Tick마다 보이는 행의 문제를 다시 찾는다.
    static constexpr uint32 TicksPerRefresh = 30;

    VirtualTextureStatusDetails(EditorWorldServices& services,
                                VirtualTextureStatusQueries&& queries) noexcept;
    ~VirtualTextureStatusDetails();

    VirtualTextureStatusDetails(const VirtualTextureStatusDetails&) = delete;
    VirtualTextureStatusDetails& operator=(const VirtualTextureStatusDetails&) = delete;

    // 세 클래스의 배치를 layouts에 등록한다. 오류: InspectorClassLayouts::Register의 것. 실패하면
    // 아무것도 등록하지 않은 상태다.
    Result<void> Register(InspectorClassLayouts& layouts) noexcept;
    // 등록하지 않았으면 아무 일도 없다.
    void Unregister() noexcept;

    // 셸 프레임마다 부른다. 볼륨에 그리는 물체를 찾는 중인 행은 매번, 나머지는 TicksPerRefresh마다
    // 다시 찾는다.
    void Tick() noexcept;
    // 찾는 중인 행이 있어 다음 프레임을 바로 돌려야 하는지다.
    bool NeedsFrames() const noexcept {
        return isSearching_;
    }

    // targets의 문제를 되풀이 없이 out에 더한다. 볼륨에 그리는 물체를 아직 찾는 중이면 거짓을
    // 돌려준다. registry가 열린 편집 World의 것이 아니면 더하지 않는다. 지워진 target은 건너뛴다.
    // 오류: 등록을 푼 뒤 NotReady, 할당 실패, 객체를 읽지 못함.
    Result<bool> Collect(const ObjectRegistry& registry, Span<const ObjectHandle> targets,
                         Array<VirtualTextureStatusIssue>& out) noexcept;

private:
    Result<void> Layout(InspectorLayoutBuilder& layout) noexcept;
    // registry가 열린 편집 World의 것인지다.
    bool IsOpen(const ObjectRegistry& registry) const noexcept;

    EditorWorldServices& services_;
    VirtualTextureStatusQueries queries_;
    VolumePainterSearches painters_;
    InspectorClassLayouts* layouts_ = nullptr;
    // 만든 행이다. 사라진 것은 다음 배치 때 뺀다.
    Array<WeakPtr<VirtualTextureStatusRow>> rows_;
    uint32 ticks_ = 0;
    bool isSearching_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
