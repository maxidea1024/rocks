#pragma once

#include <Core/Containers/Span.h>
#include <Localization/Loc.h>
#include <Meta/TypeSchema.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 새 에셋을 만드는 방법이다.
enum class AudioAssetCreation : uint8 {
    // New Asset 메뉴에 없다(임포트나 다른 에셋에서 만든다).
    None,
    // 기본값 객체를 저장한다.
    Defaults,
    // 처음 노드가 든 그래프를 저장한다(SoundGraphEditorRegistration).
    Graph
};

// 오디오 에셋 종류 하나다(Docs/Design/AudioSystem 3.67.3절).
struct AudioAssetKind {
    TypeId type{};
    TextLiteral text;
    ui::VectorImageKey icon{};
    AudioAssetCreation creation = AudioAssetCreation::None;
    // 만들기 메뉴에서 Audio 아래에 한 겹 더 두는 하위 메뉴다(null이면 없음).
    const TextLiteral* menu = nullptr;
    // 만들기 메뉴에서 이 종류가 놓이는 머리글이다(null이면 머리글 없는 앞 묶음). menu가 있으면 보지
    // 않는다.
    const TextLiteral* section = nullptr;
    // 그 자리에서 들을 수 있는 종류인지다.
    bool preview = false;
    // 레벨 viewport에 끌어 놓을 수 있는 소리인지다. AmbientSound를 만든다(3.63.13절).
    bool placeable = false;
};

// EditorAudio가 등록하는 종류 모두다. 순서가 만들기 메뉴에서 묶음(하위 메뉴·머리글) 안의 순서다.
// AudioAssets와 SoundGraph의 추상 아닌 에셋 타입은 모두 여기에 있어야 에셋 브라우저에서 열 수
// 있다(시험이 확인한다).
//
// 사용 예:
//   const AudioAssetKinds kinds;
//   for (const AudioAssetKind& kind : kinds.All()) { ... }
class AudioAssetKinds {
public:
    static constexpr usize Count = 35;

    AudioAssetKinds() noexcept;

    Span<const AudioAssetKind> All() const noexcept {
        return Span<const AudioAssetKind>(kinds_);
    }

private:
    AudioAssetKind kinds_[Count];
};

} // namespace rocks::editor
