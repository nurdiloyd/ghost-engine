#include "Contexts/Editor/UI/Scenes/ShellScene/EditorUIShellScene.h"

#include "BendGUI.h"
#include "Contexts/Contexts.h"
#include "Contexts/Editor/Tabs/TabService.h"
#include "Contexts/Editor/UI/Scenes/ProjectScene/EditorUIProjectScene.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Services/WindowService.h"

#include <algorithm>
#include <cmath>

float EditorUIShellScene::ContentTop()
{
    return EditorUIProjectScene::TabStripTop() + EditorUIProjectScene::TabStripHeight();
}

bool EditorUIShellScene::IsOverWindowDragArea(double pointerX, double pointerY, int windowWidth, float stripHeight)
{
    (void)pointerX;
    (void)windowWidth;
    (void)stripHeight;
    return pointerY >= 0.0 && pointerY <= ContentTop();
}

void EditorUIShellScene::DrawScene(int win_w, int win_h)
{
    // The window's own colour first: what is seen until a tab has drawn, and
    // beside a tab's picture while the window is being resized.
    BendGUI::DrawPanel(0.0f, 0.0f, (float)win_w, (float)win_h, Theme::Background);

    ShellView* shellView = Contexts::Get<TabService>()->Shell();
    if (shellView == nullptr)
    {
        return;
    }
    int framebufferWidth = 0;
    int framebufferHeight = 0;
    Contexts::Get<WindowService>()->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
    float scale = (win_w > 0 && framebufferWidth > 0) ? (float)framebufferWidth / (float)win_w : 1.0f;
    int contentTopPixels = (int)std::lround(ContentTop() * scale);
    int contentHeight = std::max(framebufferHeight - contentTopPixels, 0);
    // From the framebuffer's bottom-left corner: a tab's part is its bottom.
    shellView->Draw(0, 0, framebufferWidth, contentHeight);
}
