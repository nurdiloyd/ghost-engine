#include "Contexts/Editor/UI/UIService.h"
#include "Contexts/Services/AgentServer.h"
#include "Contexts/Services/FrameTiming.h"
#include "Contexts/Services/WindowService.h"
#include "Contexts/Editor/UI/EditorUI.h"
#include <iostream>
#include "Contexts/Services/LogService.h"
#include "Contexts/Contexts.h"


void UIService::Bind() {
    LogService::Log("[UIService] Pending EditorUI initialization...");
}

void UIService::CreateEditorUI()
{
    WindowService* winSvc = Contexts::Get<WindowService>();

    if (winSvc) {
        LogService::Log("[UIService] Constructing EditorUI...");
        editorUI = new EditorUI();
    }
}

void UIService::Update() {
    if (!editorUI) {
        CreateEditorUI();
    }

    if (editorUI) {
        editorUI->Render();
    }

    // After the frame is drawn, so an agent's screenshot is a picture of a
    // finished frame: one asked for while a frame without the game's picture
    // was being drawn waits for the next, which has it (TabService::IsUnseen).
    // Nothing records then, so nothing else is served below.
    bool isWholeFrame = editorUI == nullptr || !editorUI->IsGamePictureLeftOut();
    if (isWholeFrame)
    {
        FrameTiming::Section screenshotSection("editor: screenshots served");
        Contexts::Get<AgentServer>()->ServePendingScreenshot();
    }

    // After the screenshot, so what the overlay draws is on screen for the user
    // and in no agent's picture — but for one that asked for it.
    FrameTiming::Section overlaySection("editor: agent overlay");
    if (editorUI) {
        editorUI->DrawOverlay();
    }
    if (isWholeFrame)
    {
        Contexts::Get<AgentServer>()->ServePendingScreenshot(true);
    }
}

void UIService::Shutdown() {
    delete editorUI;
    editorUI = nullptr;
}
