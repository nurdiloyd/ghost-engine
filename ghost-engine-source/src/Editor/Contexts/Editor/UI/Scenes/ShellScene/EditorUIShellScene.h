#pragma once

#include "Contexts/Editor/UI/Scenes/AEditorUIScene.h"

// THE SHELL'S SCREEN (.claude/plans/editor-tabs-shell.md): what the process
// that owns a window with tabs draws under its tab strip, which is nothing of
// its own. The picture there is the tab in front's, drawn by that tab's
// process into textures the two share (ShellView), on the window's background
// until the first of them is there. The strip, the window's buttons and the
// questions the window asks are EditorUI's, drawn over it as over any screen.
class EditorUIShellScene : public AEditorUIScene
{
public:
    explicit EditorUIShellScene(EditorUI& in_ui) : AEditorUIScene(in_ui) {}

    void DrawScene(int win_w, int win_h) override;
    // The window is held by the strip alone: everything below it is a tab's.
    bool IsOverWindowDragArea(double pointerX, double pointerY, int windowWidth, float stripHeight) override;

    // Where a tab's part of the window begins, in window points from its top:
    // below the strip.
    static float ContentTop();
};
