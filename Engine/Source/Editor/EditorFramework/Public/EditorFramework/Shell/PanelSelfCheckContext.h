#pragma once

#include <Core/Delegate.h>
#include <Core/Text/StringView.h>
#include <Input/InputEvent.h>
#include <Object/AssetId.h>

namespace rocks::ui {
class Element;
}

namespace rocks::editor {

class PanelRegistry;

// 패널 검사가 화면을 파일로 남기는 함수다: 셸 프레임을 그린 뒤 주 창을 캡처해 self-test 출력
// 폴더(Saved/RocksStrata)의 fileName(PPM)에 쓴다. 실패는 Error 로그와 거짓이다.
using PanelSelfCheckCapture = Delegate<bool(StringView fileName)>;
// PanelSelfCheckCapture와 같되 element가 놓인 창을 캡처한다.
using PanelSelfCheckElementCapture =
    Delegate<bool(const ui::Element& element, StringView fileName)>;
// 패널 검사가 연 대화상자(활성 모달 창)에 키를 보내고 셸 프레임을 그리는 함수다. 열린 모달이 없거나
// 창이 키를 받지 않으면 거짓이다.
using PanelSelfCheckModalKey = Delegate<bool(const input::InputEvent& key)>;
// 패널 검사가 에셋 편집 창을 보는 함수다(36장 36.3절 20): id의 창이 열렸는지 답하거나, 그 창을
// 닫고 셸 프레임을 그린다(닫으면 참). 셸 에셋 편집기 host(ShellAssetEditors)가 없으면 거짓이다.
using PanelSelfCheckAssetEditor = Delegate<bool(AssetId asset)>;
// 패널 검사가 셸 프레임을 그리는 함수다(창 집합 Step — 장면 프레임·렌더 통지가 돈다). 실패는
// 거짓이다.
using PanelSelfCheckDrawFrames = Delegate<bool()>;
// 창 그림이 지난번 부른 때와 얼마나 달라졌는지다: 색이 뚜렷이 다른 픽셀의 몫(0–1)을 주고 지금
// 그림을 기억한다. 처음 부르면 0이다. 그림을 찍지 못하면 음수다.
using PanelSelfCheckImageChange = Delegate<float()>;
// 간직한 창 그림과 견주는 함수다. keeps가 참이면 지금 그림을 간직하고 0을 준다. 거짓이면 간직한
// 그림과 어느 색 채널이든 tolerance(sRGB 8bit)보다 크게 다른 픽셀의 몫(0–1)이다. tolerance가 0이면
// 눈에 뚜렷한 차이만 센다. 그림을 찍지 못하면 음수다.
using PanelSelfCheckKeptImage = Delegate<float(bool keeps, int32 tolerance)>;

// 셸 self-test가 확장 패널 검사(PanelSelfCheck)에 넘기는 문맥이다(Docs/Design/RocksStrata
// 23-AssetImport.ko.md 23.5절 세부 6).
//
// 사용 예(기능 모듈의 검사):
//   bool Check(ui::Element& content, const PanelSelfCheckContext& context) noexcept {
//       return CheckBrowse(content) && (!context.scratchProject || CheckImport(content));
//   }
struct PanelSelfCheckContext {
    // 참이면 열린 프로젝트가 self-test가 만든 버려도 되는 프로젝트다(23장 STD58 — 검사가 콘텐츠를
    // 만들고 지워도 된다). 거짓이면 사용자 프로젝트라 콘텐츠를 바꾸지 않는다.
    bool scratchProject = false;
    // 화면 캡처다(29장 29.5절 — 패널이 보이는 상태를 파일로 남긴다). 비어 있으면 캡처하지 않는다.
    PanelSelfCheckCapture capture{};
    // 활성 모달 창(패널이 연 대화상자)을 그려 캡처한다(36장 36.3절 23 — 열린 모달이 없으면 Error와
    // 거짓). 비어 있으면 캡처하지 않는다.
    PanelSelfCheckCapture captureModal{};
    // 활성 모달 창에 키를 보낸다(이름 상자의 Enter 등). 비어 있으면 대화상자에 답해야 하는 검사를
    // 하지 않는다.
    PanelSelfCheckModalKey sendModalKey{};
    // 창 밖에 띄운 탭의 내용이 놓인 창을 캡처한다(MeshEditor 12.3절). 에셋 창 검사가 채운다. 비어
    // 있으면 캡처하지 않는다.
    PanelSelfCheckElementCapture captureElement{};
    // 주 창을 알림이 보이는 채로 캡처한다. 알림은 주 창에만 뜨고 capture는 알림을 숨기므로, 검사가
    // 낸 알림의 모양을 남길 때 쓴다. 떠 있는 알림이 없으면 Error와 거짓이다. 비어 있으면 캡처하지
    // 않는다.
    PanelSelfCheckCapture captureNotifications{};
    // 셸 패널 등록부다(29장 ST6d3b — 검사가 다른 패널의 등록·열림을 본다). 셸 검사가 채우고
    // 검사 동안 산다.
    const PanelRegistry* panels = nullptr;
    // self-test가 Inspector에 보일지 볼 게임 타입의 도구 이름이다(30장 30.4절 9 ST7e2 —
    // `--self-test-type=<이름>`). 비면 게임 타입 검사를 하지 않는다. 셸 self-test가 끝날 때까지
    // 산다.
    StringView selfTestType{};
    // 참이면 self-test가 Sparks 프로그램을 실었다(`--self-test-scripts=<.rocksproject>`). 거짓이면
    // Sparks 클래스가 있어야 하는 검사를 하지 않는다.
    bool hasScripts = false;
    // 에셋 편집 창이 열렸는지·닫기다(36장 36.3절 20 — Outliner Edit 검사가 연 창을 뒤 검사 전에
    // 닫는다). 비어 있으면 그 검사를 하지 않는다.
    PanelSelfCheckAssetEditor assetEditorOpen{};
    PanelSelfCheckAssetEditor closeAssetEditor{};
    // 셸 프레임을 그린다(Docs/Design/RocksStrata 42.9절 6 — viewport picking 검사가 결과 도착까지
    // 프레임을 돌린다). 비어 있으면 그 검사를 하지 않는다.
    PanelSelfCheckDrawFrames drawFrames{};
    // 창 그림이 바뀐 몫이다(Docs/Design/TextureEditor.ko.md 7.4절 — 값을 바꾸면 GPU 그림이 정말
    // 바뀌는지 본다). 비어 있으면 그 검사를 하지 않는다.
    PanelSelfCheckImageChange imageChange{};
    // 바꿨다가 되돌린 값이 처음 그림으로 돌아오는지 본다. 비어 있으면 그 검사를 하지 않는다.
    PanelSelfCheckKeptImage keptImage{};
    // 참이면 셸 검사가 self-test 프로젝트에 시험 에셋(사운드 clip·그래프, 메시)을 만든 뒤 다시 부른
    // 검사다. 처음 검사 때는 에셋이 없어 보지 못한 것만 본다(에셋 브라우저의 미리듣기 —
    // Docs/Design/AudioSystem 3.60.5절).
    bool sampleAssets = false;
    // 참이면 다른 검사 없이 창이 에셋을 다 보일 때까지 drawFrames로 기다리기만 한다. 화면이 선 뒤를
    // 보는 검사가 그 창의 검사를 되풀이하지 않게 한다(에셋 편집기 창 — Docs/Design/RocksStrata
    // 16.15절). 지금은 메시 편집기만 읽는다.
    bool waitsOnly = false;
    // null이 아니면 다른 검사 없이 이 에셋의 문맥 메뉴를 열어 menuFileName으로 캡처만 한다. 기능
    // 모듈이 종류 메뉴에 더한 묶음의 모습을 남긴다(에셋 브라우저 — Docs/Design/RocksStrata 58.6절).
    AssetId menuAsset{};
    StringView menuFileName{};
};

} // namespace rocks::editor
