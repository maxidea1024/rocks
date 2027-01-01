#pragma once

#include "AgentChatAttachment.h"
#include "AgentObjectIds.h"
#include "AssistantMention.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class RingLogSink;
class TypeRegistry;

} // namespace rocks

namespace rocks::raster {

struct RasterImage;

} // namespace rocks::raster

namespace rocks::editor {

class EditorAssetSession;
class EditorLevelSession;
struct ElementHelpSubject;

// 에디터의 것을 말에 붙일 것으로 만든다(Docs/Design/EditorAgent 1.3절). 객체는 도구와 같은 번호로
// 적으므로 에이전트가 바로 쓸 수 있다.
//
// 게임 스레드 전용이다. 받은 세션은 이 객체보다 오래 산다. nullptr이면 그것은 붙일 수 없다.
class AssistantAttachments final {
public:
    // 하나씩 칩으로 보이는 선택의 수다. 넘으면 칩 하나로 모은다.
    static constexpr usize MaxSelectionChips = 3;
    // 에이전트에게 이름까지 말하는 선택의 수다. 넘으면 나머지는 수로 말한다.
    static constexpr usize MaxListedSelection = 12;
    static constexpr usize MaxLogLines = 20;
    // 로그 한 줄과 툴팁의 상한이다. 까닭과 파일 자리가 줄 끝에 있으므로 이름보다 길게 보낸다.
    static constexpr usize MaxLineBytes = 600;
    // 사용자가 고른 로그 줄의 상한이다.
    static constexpr usize MaxPickedLogLines = 100;
    // 말 하나에 붙는 그림의 수다.
    static constexpr usize MaxPictures = 5;
    // 프로젝트 밖의 파일을 내용으로 보내는 상한이다.
    static constexpr uint64 MaxContentBytes = uint64{100} << 10;

    AssistantAttachments(Allocator& allocator, AgentObjectIds& ids, EditorLevelSession* levels,
                         EditorAssetSession* assets, TypeRegistry* types) noexcept;

    // 선택이 바뀔 때마다 커진다. 레벨이 없으면 0이다.
    uint64 SelectionSerial() const noexcept;
    // 지금 고른 것을 out 뒤에 붙인다.
    void AddSelection(Array<AgentChatAttachment>& out) noexcept;

    // selection에서 attached에 이미 있는 객체를 뺀다. 같은 것이 두 번 보이거나 가지 않게 한다.
    // dropped가 있으면 뺀 것을 그 뒤에 옮긴다.
    static void DropRepeated(Array<AgentChatAttachment>& selection,
                             Span<const AgentChatAttachment> attached,
                             Array<AgentChatAttachment>* dropped = nullptr) noexcept;

    // 만들지 못하면(지운 Actor, 없는 에셋) 거짓이고 out은 그대로다. 이미 붙은 것이면 새것으로 그
    // 자리를 바꾼다.
    bool AddActor(ObjectHandle actor, Array<AgentChatAttachment>& out) noexcept;
    // path는 /Game/…이다.
    bool AddAsset(StringView path, Array<AgentChatAttachment>& out) noexcept;
    bool AddAsset(AssetId asset, Array<AgentChatAttachment>& out) noexcept;
    // 디스크의 파일이다. 그림이면 AddPicture와 같다. 글은 경로만 보내고 에이전트가 읽는다. 프로젝트
    // 밖의 짧은 글은 에이전트가 읽을 수 없으므로 내용도 보낸다. takesPictures가 거짓이면 그림도
    // 경로만 보낸다.
    bool AddFile(StringView path, bool takesPictures, Array<AgentChatAttachment>& out) noexcept;
    // 그림 파일의 내용이다. path는 디스크의 자리이고 없으면 빈 글이다. 읽지 못하면 거짓이다.
    bool AddPicture(Span<const uint8> file, StringView path,
                    Array<AgentChatAttachment>& out) noexcept;
    // 화면에서 읽은 그림이다.
    bool AddScreen(const raster::RasterImage& image, StringView name, StringView detail,
                   Array<AgentChatAttachment>& out) noexcept;
    static bool HasPictureRoom(Span<const AgentChatAttachment> attached) noexcept;
    // F1로 물은 화면 요소다. 이름과 툴팁이 모두 비었으면 거짓이다.
    bool AddElement(const ElementHelpSubject& subject, Array<AgentChatAttachment>& out) noexcept;
    // 마지막 경고와 오류들이다. 없으면 거짓이다.
    bool AddLog(RingLogSink& log, Array<AgentChatAttachment>& out) noexcept;
    // 사용자가 고른 로그의 줄들이다. 비면 거짓이다. 많으면 뒤의 것을 남긴다.
    bool AddLogLines(StringView lines, Array<AgentChatAttachment>& out) noexcept;

    // text로 시작하는 것을 먼저, 그다음 text가 든 것을 찾는다. Actor가 에셋보다 앞이다.
    void Search(StringView text, usize limit, Array<AssistantMention>& out) noexcept;

private:
    bool FinishPicture(const raster::RasterImage& image, const StringBuilderBase& name,
                       const StringBuilderBase& detail, Array<AgentChatAttachment>& out) noexcept;
    void SearchActors(StringView text, bool starts, usize limit,
                      Array<AssistantMention>& out) noexcept;
    void SearchAssets(StringView text, bool starts, usize limit,
                      Array<AssistantMention>& out) noexcept;

    Allocator& allocator_;
    AgentObjectIds& ids_;
    EditorLevelSession* levels_;
    EditorAssetSession* assets_;
    TypeRegistry* types_;
};

} // namespace rocks::editor
